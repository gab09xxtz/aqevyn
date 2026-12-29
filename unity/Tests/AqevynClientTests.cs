using System.Collections.Generic;
using NUnit.Framework;

namespace AQEVYN.Tests
{
    public class AqevynClientTests
    {
        [Test]
        public void SerializeMetadata_ProducesJsonObject()
        {
            string json = AqevynClient.SerializeMetadata(new Dictionary<string, string> { ["source"] = "level_1" });
            Assert.AreEqual("{\"source\":\"level_1\"}", json);
        }

        [Test]
        public void SerializeMetadata_EscapesSpecialCharacters()
        {
            string json = AqevynClient.SerializeMetadata(new Dictionary<string, string> { ["quote"] = "a\"b" });
            Assert.AreEqual("{\"quote\":\"a\\\"b\"}", json);
        }

        [Test]
        public void SerializeMetadata_ReturnsNullForEmptyMetadata()
        {
            Assert.IsNull(AqevynClient.SerializeMetadata(null));
            Assert.IsNull(AqevynClient.SerializeMetadata(new Dictionary<string, string>()));
        }

        [Test]
        public void AttachMetadata_AddsFieldToPayload()
        {
            string body = AqevynClient.AttachMetadata("{\"game_slug\":\"demo\",\"achievement_id\":\"first_win\"}",
                new Dictionary<string, string> { ["source"] = "menu" });
            Assert.AreEqual("{\"game_slug\":\"demo\",\"achievement_id\":\"first_win\",\"metadata\":{\"source\":\"menu\"}}", body);
        }

        [Test]
        public void ReadJwtExpiry_ReadsExpClaim()
        {
            string payload = System.Convert.ToBase64String(
                    System.Text.Encoding.UTF8.GetBytes("{\"sub\":\"player\",\"exp\":1700000000}"))
                .TrimEnd('=').Replace('+', '-').Replace('/', '_');
            Assert.AreEqual(1700000000L, AqevynClient.ReadJwtExpiry("header." + payload + ".sig"));
        }

        [Test]
        public void ReadJwtExpiry_RejectsMalformedToken()
        {
            Assert.AreEqual(0L, AqevynClient.ReadJwtExpiry("not-a-jwt"));
        }
    }
}
